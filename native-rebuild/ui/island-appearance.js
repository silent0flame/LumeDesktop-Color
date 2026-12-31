import {escapeHTML as h} from './dom.js';
import {t} from './localization.js';

const maxLooks=8;
const modes=['solid','gradient','cover'];
const directions=['to right','to bottom','to bottom right','to top right'];
export const defaultPaint=()=>({mode:'solid',from:0x508eff,to:0xa882ff,direction:0});
export const tintActive=p=>!!p.tint||!!p.paint&&p.paint.mode!=='solid';
const integer=(value,max)=>Number.isInteger(value)&&value>=0&&value<=max;
const fields=(obj,keys)=>obj!==null&&typeof obj==='object'&&!Array.isArray(obj)&&
  Object.keys(obj).length===keys.length&&keys.every(k=>Object.hasOwn(obj,k));
const validName=name=>typeof name==='string'&&name.length>0&&name.length<=24&&name===name.trim()&&
  !/[\u0000-\u001f\u007f\ud800-\udfff]/u.test(name);
export const validPaint=p=>fields(p,['mode','from','to','direction'])&&modes.includes(p.mode)&&
  integer(p.from,0xffffff)&&integer(p.to,0xffffff)&&integer(p.direction,3);
export const validLooks=looks=>Array.isArray(looks)&&looks.length<=maxLooks&&looks.every(x=>
  fields(x,['name','shape','material','size','paint','tint','tintStrength'])&&validName(x.name)&&
  ['standard','capsule'].includes(x.shape)&&['none','liquid-glass','frosted-glass','acrylic'].includes(x.material)&&
  ['small','standard','large'].includes(x.size)&&validPaint(x.paint)&&integer(x.tint,0x1000000)&&integer(x.tintStrength,100))&&
  new Set(looks.map(x=>x.name)).size===looks.length;
export function validAppearanceCommand(action,data){
  if(action==='paint')return fields(data,['paint'])&&validPaint(data.paint);
  return ['save','replace','remove','apply'].includes(action)&&fields(data,['name'])&&validName(data.name);
}

const hex=rgb=>'#'+rgb.toString(16).padStart(6,'0');
const gradient=p=>`linear-gradient(${directions[p.direction]},${hex(p.from)},${hex(p.to)})`;
const modeLabels=()=>[t('单色','Solid'),t('渐变','Gradient'),t('封面','Cover')];
export function paintControls(p,solid,disabled){
  const paint=p.paint??defaultPaint(),off=disabled?'disabled':'';
  const swap=t('交换起止色','Swap colors');
  const labels=[t('向右','Right'),t('向下','Down'),t('右下','Down right'),t('右上','Up right')];
  return `<div class="island-paint">
    <div class="island-appearance__segments" role="group" aria-labelledby="island-tint-label">
      ${modes.map((mode,i)=>`<button type="button" data-tint-mode="${mode}" aria-pressed="${paint.mode===mode}" ${off}>${modeLabels()[i]}</button>`).join('')}
    </div>
    <div data-paint-panel="solid" ${paint.mode==='solid'?'':'hidden'}>${solid}</div>
    <div data-paint-panel="gradient" ${paint.mode==='gradient'?'':'hidden'}>
      <div class="island-gradient" style="background:${gradient(paint)}">
        <input type="color" data-gradient-color="from" aria-label="${t('起始色','Start color')}" value="${hex(paint.from)}" ${off}>
        <button type="button" data-gradient-swap title="${swap}" aria-label="${swap}" ${off}>⇄</button>
        <input type="color" data-gradient-color="to" aria-label="${t('结束色','End color')}" value="${hex(paint.to)}" ${off}>
      </div>
      <div class="island-appearance__segments" role="group" aria-label="${t('渐变方向','Gradient direction')}">
        ${['→','↓','↘','↗'].map((arrow,i)=>`<button type="button" data-gradient-direction="${i}" title="${labels[i]}" aria-label="${labels[i]}" aria-pressed="${paint.direction===i}" ${off}>${arrow}</button>`).join('')}
      </div>
    </div>
    <p data-paint-panel="cover" ${paint.mode==='cover'?'':'hidden'}>${t('桌面跟随当前媒体的封面配色，无封面时使用单色设置。预览使用示例封面。','Follows the media artwork, falling back to Solid when unavailable. Preview uses sample artwork.')}</p>
  </div>`;
}

function matchesLook(p,x){
  const paint=p.paint??defaultPaint();
  return p.material===x.material&&p.size===x.size&&p.shape===x.shape&&p.tint===x.tint&&p.tintStrength===x.tintStrength&&
    paint.mode===x.paint.mode&&paint.from===x.paint.from&&paint.to===x.paint.to&&paint.direction===x.paint.direction;
}
function lookRows(looks,disabled,p){
  const material={none:t('纯黑','Black'),'liquid-glass':t('液态玻璃','Liquid glass'),'frosted-glass':t('磨砂玻璃','Frosted glass'),acrylic:t('亚克力','Acrylic')};
  const size={small:t('小','Small'),standard:t('标准','Standard'),large:t('大','Large')};
  const actions=[['apply',t('应用','Apply')],['replace',t('覆盖','Replace')],['remove',t('删除','Delete')]];
  return looks.map((look,index)=>{
    const {paint,tint,name}=look;
    const color=paint.mode==='gradient'?gradient(paint):tint?hex(tint-1):'#101116';
    const info=[modeLabels()[modes.indexOf(paint.mode)],material[look.material],look.shape==='capsule'?t('胶囊','Capsule'):t('标准形态','Standard shape'),size[look.size]];
    if(tintActive(look))info.push(look.tintStrength+'%');
    return `<div class="island-look" data-look-index="${index}" aria-current="${matchesLook(p,look)}">
      <span class="island-look__chip" style="background:${color}" aria-hidden="true">${paint.mode==='cover'?'♫':''}</span>
      <div class="island-look__info"><strong dir="auto" title="${h(name)}">${h(name)}</strong><small><span>${t('当前','Current')} · </span>${info.join(' · ')}</small></div>
      <div class="island-look__actions" role="group" aria-label="${h(name)}">
        ${actions.map(([action,label])=>`<button type="button" data-look-action="${action}" ${disabled?'disabled':''}>${label}</button>`).join('')}
      </div>
      <div class="island-look__confirm" hidden>
        <button type="button" data-look-action="cancel">${t('取消','Cancel')}</button>
        <button type="button" data-look-action="confirm"></button>
      </div>
    </div>`;
  }).join('');
}
export function lookControls(p,disabled){
  const looks=p.looks??[];
  return `<details class="island-looks" data-island-looks>
    <summary>${t('外观方案','Saved looks')}<span data-look-count>${looks.length} / ${maxLooks}</span></summary>
    <p>${t('保存当前形态、大小、材质和配色。应用方案会保留组件布局和高级材质参数。','Save the current shape, size, material and colors. Applying a look keeps your widgets and advanced material settings.')}</p>
    <div class="island-looks__save">
      <input type="text" maxlength="24" data-look-name aria-label="${t('方案名称','Look name')}" placeholder="${t('方案名称','Look name')}" autocomplete="off" ${disabled||looks.length>=maxLooks?'disabled':''}>
      <button type="button" data-look-action="save" disabled>${t('保存当前外观','Save current look')}</button>
    </div>
    <div class="island-looks__hint" data-look-hint role="status">${lookHint('',looks)}</div>
    <div data-look-list data-looks="${h(JSON.stringify(looks))}">${lookRows(looks,disabled,p)}</div>
  </details>`;
}
function lookHint(name,looks){
  if(looks.length>=maxLooks)return t('已保存 8 个方案，可覆盖或删除已有方案。','All 8 slots are in use. Replace or delete a look.');
  if(name&&!validName(name))return t('请输入有效的方案名称，最多 24 个字符。','Enter a valid name up to 24 characters.');
  if(looks.some(x=>x.name===name))return t('名称已存在，可在下方覆盖该方案。','This name is in use. Replace the look below.');
  return '';
}
function syncName(panel,looks,disabled){
  const input=panel.querySelector('[data-look-name]'),name=input.value.trim();
  const hint=lookHint(name,looks);
  panel.querySelector('[data-look-hint]').textContent=hint;
  panel.querySelector('[data-look-action="save"]').disabled=disabled||!name||!!hint;
  input.readOnly=disabled||looks.length>=maxLooks;
  input.disabled=input.readOnly&&input.ownerDocument.activeElement!==input;
}
export function syncAppearance(home,p,disabled,syncBusy){
  const paint=p.paint??defaultPaint(),looks=p.looks??[];
  const controls=home.querySelector('.island-paint');
  controls.querySelectorAll('[data-tint-mode]').forEach(b=>b.setAttribute('aria-pressed',String(b.dataset.tintMode===paint.mode)));
  controls.querySelectorAll('[data-paint-panel]').forEach(el=>el.hidden=el.dataset.paintPanel!==paint.mode);
  controls.querySelectorAll('[data-gradient-color]').forEach(el=>{el.value=hex(paint[el.dataset.gradientColor]);});
  controls.querySelectorAll('[data-gradient-direction]').forEach(b=>b.setAttribute('aria-pressed',String(Number(b.dataset.gradientDirection)===paint.direction)));
  controls.querySelector('.island-gradient').style.background=gradient(paint);
  controls.querySelectorAll('[data-tint-mode],[data-gradient-color],[data-gradient-swap],[data-gradient-direction]').forEach(b=>syncBusy(b));
  const panel=home.querySelector('[data-island-looks]'),list=panel.querySelector('[data-look-list]');
  const key=JSON.stringify(looks);
  if(list.dataset.looks!==key){
    list.dataset.looks=key;
    list.innerHTML=lookRows(looks,disabled,p);
    panel.querySelector('[data-look-count]').textContent=looks.length+' / '+maxLooks;
    const input=panel.querySelector('[data-look-name]');
    if(looks.some(x=>x.name===input.dataset.saving))input.value='';
  }
  if(!disabled)delete panel.querySelector('[data-look-name]').dataset.saving;
  list.querySelectorAll('[data-look-index]').forEach(row=>row.setAttribute('aria-current',String(matchesLook(p,looks[Number(row.dataset.lookIndex)]))));
  list.querySelectorAll('button').forEach(b=>syncBusy(b));
  syncName(panel,looks,disabled);
}

export function mountIslandAppearance(root,getState,send){
  const blocked=()=>['loading','saving','unavailable'].includes(getState().dynamicIslandStatus);
  function update(changes){
    const paint=getState().dynamicIsland.paint??defaultPaint();
    if(!blocked()&&Object.keys(changes).some(key=>paint[key]!==changes[key]))send('paint',{paint:{...paint,...changes}});
  }
  root.addEventListener('change',({target})=>{
    if(target.matches('[data-gradient-color]'))update({[target.dataset.gradientColor]:parseInt(target.value.slice(1),16)});
  });
  root.addEventListener('input',({target})=>{
    if(target.matches('[data-look-name]'))syncName(target.closest('[data-island-looks]'),getState().dynamicIsland.looks??[],blocked());
  });
  root.addEventListener('keydown',event=>{
    if(event.key==='Enter'&&!event.isComposing&&event.target.matches('[data-look-name]')){
      event.preventDefault();
      event.target.closest('[data-island-looks]').querySelector('[data-look-action="save"]').click();
    }
  });
  root.addEventListener('click',event=>{
    const button=event.target.closest('[data-tint-mode],[data-gradient-swap],[data-gradient-direction],[data-look-action]');
    if(!button||button.disabled||blocked())return;
    const {tintMode,gradientDirection,lookAction}=button.dataset;
    if(tintMode)return update({mode:tintMode});
    if(gradientDirection!==undefined)return update({direction:Number(gradientDirection)});
    const {paint,looks}=getState().dynamicIsland;
    if(button.hasAttribute('data-gradient-swap'))return update({from:paint.to,to:paint.from});
    if(lookAction==='save'){
      const input=button.closest('[data-island-looks]').querySelector('[data-look-name]');
      const name=input.value.trim();
      if(validName(name)&&!lookHint(name,looks)){input.dataset.saving=name;send('save',{name});}
      return;
    }
    const row=button.closest('[data-look-index]'),name=looks[Number(row.dataset.lookIndex)].name;
    if(lookAction==='apply')return send('apply',{name});
    const actions=row.querySelector('.island-look__actions'),confirm=row.querySelector('.island-look__confirm');
    if(lookAction==='cancel'||lookAction==='confirm'){
      confirm.hidden=true;actions.hidden=false;
      actions.querySelector(`[data-look-action="${confirm.dataset.action}"]`).focus();
      if(lookAction==='confirm')send(confirm.dataset.action,{name});
      return;
    }
    actions.hidden=true;confirm.hidden=false;confirm.dataset.action=lookAction;
    confirm.querySelector('[data-look-action="confirm"]').textContent=lookAction==='remove'?t('确认删除','Delete look'):t('确认覆盖','Replace look');
    confirm.querySelector('[data-look-action="cancel"]').focus();
  });
}
