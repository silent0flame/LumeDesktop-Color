import {escapeHTML as h} from './dom.js';
import {settingsFrame,settingsGroup,settingsSelect,syncSettingsControlBusy,syncSettingsSelect,settingsReset,settingsColor,syncSettingsColor} from './settings-frame.js';
import {settingsRange,syncSettingsRange} from './settings-range.js';
import {t} from './localization.js';

// Each style keeps its own bar settings; the sliders edit the style in use.
const styles=()=>[['pulse',t('样式一','Style 1')],['blocks',t('样式二','Style 2')],['waves',t('样式三','Style 3')]];
const forms=()=>[['curve',t('平滑波浪','Smooth wave')],['bars',t('经典柱条','Classic bars')]];
const form=s=>s[s.style].form??'curve';
const px=t(' px',' px');
const motionRanges=s=>[
  ['spectrum-sensitivity',t('灵敏度','Sensitivity'),s[s.style].sensitivity??100,50,200,'%',`${s.style}.sensitivity`],
  ['spectrum-amplitude',t('跳动幅度','Amplitude'),s[s.style].amplitude??100,50,200,'%',`${s.style}.amplitude`],
  ['spectrum-fall-speed',t('回落速度','Fall speed'),s[s.style].fallSpeed??100,50,200,'%',`${s.style}.fallSpeed`],
];
const shapeRanges=s=>[
  ['spectrum-size',t('组件大小','Widget size'),s.scale,50,300,'%','size'],
  ['spectrum-bar-width',t('线条宽度','Bar width'),s[s.style].barWidth,2,24,px,`${s.style}.barWidth`],
  ['spectrum-bar-gap',form(s)==='curve'?t('采样间隔','Sample spacing'):t('线条间隔','Bar spacing'),s[s.style].barGap,0,12,px,`${s.style}.barGap`],
];

export function spectrumStatus(state) {
  if(state.spectrumStatus==='saving')return '';
  if(state.spectrumStatus==='loading')return t('正在读取设置...','Loading settings...');
  if(state.spectrumStatus==='unavailable')return t('桌面宿主未连接，频谱设置未保存','Desktop host disconnected. Spectrum settings were not saved.');
  if(state.spectrumStatus==='error')return {
    runtime:t('音频频谱启动失败，请检查声音输出设备','Could not start the audio spectrum. Check your sound output device.'),
    layer:t('无法把音频频谱放到桌面层，可能有更高权限的覆盖窗口；请关闭后重试','Could not place the audio spectrum on the desktop layer. A higher-privilege overlay may block it; close it and try again.'),
    save:t('频谱设置保存失败，已恢复此前设置，请重试','Could not save spectrum settings. Previous settings restored. Please try again.'),
    rollback:t('音频频谱恢复失败，请重新启用组件','Could not restore the audio spectrum. Enable it again.'),
  }[state.spectrumError] || t('频谱配置读取失败，当前使用默认设置；尚未保存','Could not load spectrum settings. Using defaults; not yet saved.');
  if(state.spectrumLoadStatus==='recovered')return t('已从备份恢复频谱配置，尚未保存到主配置','Spectrum settings restored from backup; not yet saved to the main configuration.');
  return '';
}
export function spectrumNotice(state,{previousStatus,hasInlineStatus=false}={}) {
  if(hasInlineStatus)return null;
  if(['error','unavailable','recovered'].includes(state.spectrumStatus))return spectrumStatus(state);
  if(state.spectrumStatus==='saved'&&previousStatus==='saving')return t('频谱设置已应用并保存','Spectrum settings applied and saved');
  return null;
}
export function spectrumPage(state,tab='settings') {
  const description=t('跟随电脑正在播放的声音，在桌面显示彩色音频频谱。','Show a colourful audio spectrum of whatever your computer is playing.');
  const disabled=state.spectrumStatus==='saving',s=state.spectrum;
  const sliders=rows=>rows.map(([id,label,value,min,max,unit,key])=>
    `<div class="setting-row">${settingsRange(id,label,value,min,max,unit,disabled,'spectrum',key)}</div>`).join('');
  const body=tab==='settings'?
    settingsGroup(`<div class="setting-row"><label for="spectrum-style">${t('音频样式','Spectrum style')}</label>${settingsSelect('spectrum-style',t('音频样式','Spectrum style'),s.style,styles(),disabled)}</div>
      <div class="setting-row"><label for="spectrum-form">${t('跃动形式','Motion form')}</label>${settingsSelect('spectrum-form',t('跃动形式','Motion form'),form(s),forms(),disabled)}</div>`)+
    settingsGroup(sliders(motionRanges(s)),t('音乐律动','Motion'))+
    settingsGroup(sliders(shapeRanges(s)),t('大小与间距','Size and spacing'))+
    // Only 样式二 is drawn in one colour.
    `<div data-spectrum-color${s.style==='blocks'?'':' hidden'}>${settingsColor('spectrum-color',t('组件颜色','Component color'),s.color,disabled)}</div>`+
    settingsReset('spectrum-reset',disabled,{currentStyle:true}):
    `<div class="settings-details"><h3>${t('功能说明','About this widget')}</h3><p>${h(description)}</p>
    <p>${t('调高灵敏度能看清较轻的声音。跳动幅度控制整体高度，回落速度越高，节拍过后落得越快。三项设为 100% 即可还原原有律动。每种样式分别保存律动、线条宽度和间隔。','Higher sensitivity brings out quieter sounds. Amplitude controls overall height. Faster fall speeds make bars drop sooner after each beat. Set all three to 100% for the original response. Each style saves its own motion, bar width and spacing.')}</p>
    <p>${t('平滑波浪把相邻频段连成曲线，增大采样间隔可减少细小起伏。样式二使用自选颜色，样式三上下对称。每种样式都可以单独切回经典柱条。','Smooth wave joins adjacent bands into a curve. Increase sample spacing for broader crests. Style 2 uses your chosen color and Style 3 mirrors the curve. Each style can switch back to classic bars independently.')}</p>
    <p>${t('解锁后可从频谱内部的空白处拖动，拖动边缘或用「组件大小」调整大小。锁定后，右键频谱横线即可打开菜单。','When unlocked, drag from anywhere inside the spectrum. Drag an edge or use Widget size to resize. When locked, right-click the baseline to open the menu.')}</p></div>`;
  return settingsFrame({title:t('音频频谱','Audio spectrum'),description,tab,body,status:spectrumStatus(state),
    error:state.spectrumStatus==='error',scope:'spectrum'});
}
export function syncSpectrumControls(root,state) {
  const disabled=state.spectrumStatus==='saving';
  root.querySelectorAll('[data-action="spectrum-toggle"]').forEach(button=>{
    button.classList.toggle('checked',state.spectrum.enabled);
    button.setAttribute('aria-checked',String(state.spectrum.enabled));button.disabled=disabled;
  });
  syncSettingsSelect(root,'spectrum-style',state.spectrum.style,styles(),disabled);
  syncSettingsSelect(root,'spectrum-form',form(state.spectrum),forms(),disabled);
  const color=root.querySelector('[data-spectrum-color]');if(color)color.hidden=state.spectrum.style!=='blocks';
  syncSettingsColor(root,'spectrum-color',state.spectrum.color,disabled);
  for(const [id,label,value,min,max,unit,key] of [...motionRanges(state.spectrum),...shapeRanges(state.spectrum)]) {
    // Per-style sliders always address the style currently shown.
    const slider=root.querySelector(`#${id}`);if(slider)slider.dataset.numericKey=key;
    if(slider&&id==='spectrum-bar-gap'){
      root.querySelector('label[for="spectrum-bar-gap"]').textContent=label;
      slider.setAttribute('aria-label',label);
      root.querySelector('#spectrum-bar-gap-number').setAttribute('aria-label',label+unit);
    }
    syncSettingsRange(root,id,value,min,max,unit,disabled);
  }
  const reset=root.querySelector('[data-action="spectrum-reset"]');if(reset)syncSettingsControlBusy(reset,disabled);
  const status=root.querySelector('[data-settings-scope="spectrum"] .status');
  if(status) {
    status.textContent=spectrumStatus(state);status.hidden=!status.textContent;
    status.setAttribute('role',state.spectrumStatus==='error'?'alert':'status');
    status.classList.toggle('error',state.spectrumStatus==='error');
  }
}
