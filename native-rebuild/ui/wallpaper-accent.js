import {t} from './localization.js';
import {escapeHTML as h} from './dom.js';
import {modules,widgets,localizedItem} from './catalog.js';
import {accentTargets, validWallpaperAccentState} from './glass-settings-protocol.js';

const names=new Map([...modules,...widgets].map(item=>[item.id,item]));
export function wallpaperAccentMarkup(){
  const options=accentTargets.map(id=>`<label><input type="checkbox" data-accent-target="${id}">
    ${h(names.has(id)?localizedItem(names.get(id)).title:id)}</label>`).join('');
  return `<section class="wall-accent" data-wallpaper-accent>
    <div class="wall-accent__head">
      <span class="wall-accent__swatch" aria-hidden="true"></span>
      <div><h2>${t('跟随壁纸取色','Match wallpaper')}</h2>
        <span data-accent-color></span></div>
      <label class="wall-accent__toggle"><input type="checkbox" role="switch" data-accent-enabled disabled>
        ${t('自动联动','Auto sync')}</label>
    </div>
    <details>
      <summary>${t('联动设置','Sync settings')} <span data-accent-summary></span></summary>
      <fieldset disabled>
        <label class="wall-accent__range">${t('材质与灵动岛浓度','Surface and island strength')}
          <input type="range" min="0" max="100" data-accent-strength><output></output></label>
        <div class="wall-accent__items">${options}</div>
      </fieldset>
      <p>${t('勾选后，同类组件的所有实例都会跟随。取消勾选恢复各自的手动配色。多屏优先取主屏，动态壁纸使用预览图或静帧。取色失败时保留上次颜色。','Sync affects all instances of each checked component. Uncheck to restore individual colors. The primary display takes priority. Animated wallpapers use a preview or still. The last color stays if sampling fails.')}</p>
      <p>${t('浓度适用于亚克力、液态玻璃和灵动岛，0% 时使用手动配色。频谱不受浓度影响，开启封面取色时优先跟随封面。','Strength affects acrylic, liquid glass and the island. At 0% they use manual colors. The spectrum ignores strength and prefers cover colors when enabled.')}</p>
    </details>
    <span role="status" data-accent-feedback></span>
  </section>`;
}
export function mountWallpaperAccent(root,bridge,refresh=()=>{}){
  let state=null,pending=null,timer=0,error='';
  const panel=()=>root.querySelector('[data-wallpaper-accent]');
  function sync(){
    const box=panel();
    if(!box)return;
    const find=s=>box.querySelector(s);
    const current=pending??state;
    const blocked=!state||!!pending;
    const color=state?.color==null?null:'#'+state.color.toString(16).padStart(6,'0').toUpperCase();
    box.style.setProperty('--wall-color',color||'var(--raised)');
    find('[data-accent-color]').textContent=color?
      t(`最近取色  ${color}`,`Last color  ${color}`):t('等待可用的壁纸或预览图','Waiting for a wallpaper or preview');
    const toggle=find('[data-accent-enabled]');
    toggle.checked=!!current?.enabled;toggle.disabled=blocked;
    find('fieldset').disabled=blocked;
    find('[data-accent-strength]').value=current?.strength??45;
    find('output').textContent=(current?.strength??45)+'%';
    find('[data-accent-summary]').textContent=current?t(`${current.targets.length} 项`,`${current.targets.length} selected`):'';
    for(const input of box.querySelectorAll('[data-accent-target]'))input.checked=!!current?.targets.includes(input.dataset.accentTarget);
    find('[data-accent-feedback]').textContent=error;
  }
  function failed(){
    clearTimeout(timer);pending=null;error=t('未能保存联动设置，请重试。','Could not save sync settings. Try again.');sync();refresh();
  }
  root.addEventListener('input',({target})=>{
    if(target.matches('[data-accent-strength]'))panel().querySelector('output').textContent=target.value+'%';
  });
  root.addEventListener('change',({target})=>{
    if(pending||!state||!target.closest('[data-wallpaper-accent]'))return;
    const box=panel();
    const targets=[...box.querySelectorAll('[data-accent-target]:checked')].map(el=>el.dataset.accentTarget);
    const enabled=box.querySelector('[data-accent-enabled]').checked;
    if(enabled&&!targets.length){error=t('请至少选择一个组件，或先关闭自动联动。','Select a component or turn off auto sync.');sync();return;}
    const strength=box.querySelector('[data-accent-strength]').valueAsNumber;
    pending={enabled,strength,targets};error='';timer=setTimeout(failed,6000);
    sync();refresh();
    if(!bridge.glassSettings('wallpaperAccent',pending))failed();
  });
  return {sync,get busy(){return !!pending;},receive(m){
    if(m?.type!=='wallpaper-accent-state'||!validWallpaperAccentState(m))return;
    state=m;
    // Samples arrive on the same channel as save replies. An in-flight
    // color update must not release the controls before the save completes.
    if(pending&&m.saved&&(pending.enabled!==m.enabled||pending.strength!==m.strength||
      pending.targets.length!==m.targets.length||pending.targets.some(id=>!m.targets.includes(id)))){
      sync();return;
    }
    const waiting=!!pending;
    clearTimeout(timer);pending=null;error=m.saved?'':t('保存失败，已保留原设置。','Save failed. Previous settings retained.');
    sync();
    if(waiting)refresh();
  }};
}
