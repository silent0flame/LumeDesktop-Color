// Per-component surface settings. The glass controls follow LumeStudioSettings
// in material_api.h; Acrylic defaults follow acrylic_background.h.

// The components with their own set (glass_scope.h); a page exists for some.
export const glassComponents=['dock','dynamicIsland','calendar','notes','organizer','radial','music','weather','almanac','performance','todayTodo','clock','pomodoro','countdown','moments'];

// key: [min, max, step, default]
export const glassRanges={
  refThickness:[1,80,0.01,20],refFactor:[1,4,0.01,1.4],refDistance:[0,0.2,0.001,0.05],refDispersion:[0,50,0.01,7],
  tintRed:[0,255,1,255],tintGreen:[0,255,1,255],tintBlue:[0,255,1,255],tintAlpha:[0,1,0.01,0],
  blurRadius:[1,200,1,1],
  glareAngle:[-180,180,0.01,0],glareFactor:[0,120,0.01,90],glareRange:[0,100,0.01,30],glareHardness:[0,100,0.01,20],
  glareConvergence:[0,100,0.01,50],glareOppositeFactor:[0,100,0.01,80],
  fresnelFactor:[0,100,0.01,20],fresnelRange:[0,100,0.01,30],fresnelHardness:[0,100,0.01,20],
  darkEdgeFactor:[0,100,1,30],darkEdgeWidth:[0,10,0.1,1],darkEdgeRange:[0,100,1,75],darkEdgeFade:[0,100,1,67],
  darkEdgeSoftness:[0,5,0.1,0],darkEdgeLighting:[0,100,1,25],
  shadowFactor:[0,100,0.01,15],shadowExpand:[2,100,0.01,25],shadowX:[-20,20,0.1,0],shadowY:[-20,20,0.1,-10],
  // 磨砂玻璃 reads only these three.
  frostTint:[0,100,1,70],frostBlur:[0,100,1,60],frostBrightness:[0,100,1,50],
  acrylicOpacity:[0,100,1,66],acrylicBlur:[0,100,1,60],acrylicGrain:[0,100,1,12],
  // The widget's corner radius (DIP); no glass value, it shapes any material.
  cornerRadius:[0,48,1,22],
};
// The desktop widgets whose corner radius can be set.
export const cornerComponents=['dock','calendar','weather','almanac','performance','todayTodo','clock','pomodoro','countdown','moments'];
export const acrylicKeys=['acrylicColor','acrylicOpacity','acrylicBlur','acrylicGrain'];
export const glassDefaults=()=>({...Object.fromEntries(Object.entries(glassRanges).map(([key,range])=>[key,range[3]])),blurEdge:true,acrylicColor:0x203942});

const exact=(value,keys)=>!!value&&typeof value==='object'&&!Array.isArray(value)&&Object.keys(value).length===keys.length&&keys.every(key=>Object.hasOwn(value,key));
export const validGlassValue=(key,value)=>key==='blurEdge'?typeof value==='boolean':
  key==='acrylicColor'?Number.isInteger(value)&&value>=0&&value<=0xffffff:
  Object.hasOwn(glassRanges,key)&&typeof value==='number'&&Number.isFinite(value)&&value>=glassRanges[key][0]&&value<=glassRanges[key][1]&&
    (!acrylicKeys.includes(key)||Number.isInteger(value));
// A value put on its control's step and inside its range.
export function glassValue(key,value) {
  const [min,max,step]=glassRanges[key],decimals=step>=1?0:step>=0.1?1:step>=0.01?2:3;
  return Number(Math.min(max,Math.max(min,value)).toFixed(decimals));
}
export const glassDecimals=key=>{const step=glassRanges[key][2];return step>=1?0:step>=0.1?1:step>=0.01?2:3;};
export const accentTargets=[...glassComponents.filter(id=>!['notes','radial'].includes(id)),'spectrum'];
function validFollow({enabled,strength,targets}) {
  return typeof enabled==='boolean'&&Number.isInteger(strength)&&strength>=0&&strength<=100&&
    Array.isArray(targets)&&(!enabled||targets.length>0)&&targets.length<=accentTargets.length&&
    new Set(targets).size===targets.length&&targets.every(id=>accentTargets.includes(id));
}
export function validWallpaperAccentState(m){
  return exact(m,['type','version','enabled','targets','strength','color','saved'])&&
    m.type==='wallpaper-accent-state'&&m.version===1&&typeof m.saved==='boolean'&&validFollow(m)&&
    (m.color===null||validGlassValue('acrylicColor',m.color));
}
export function validGlassSettingsCommand(action,fields={}) {
  if(action==='wallpaperAccent')return exact(fields,['enabled','strength','targets'])&&validFollow(fields);
  if(action==='snapshot')return exact(fields,[]);
  if(action==='palette'){
    if(!exact(fields,['paletteId','values'])||!validPaletteId(fields.paletteId)||
       !fields.values||typeof fields.values!=='object'||Array.isArray(fields.values))return false;
    const entries=Object.entries(fields.values);
    return entries.length>0&&entries.length<=13&&entries.every(([scope,values])=>
      glassComponents.includes(scope)&&!['notes','radial'].includes(scope)&&
      (exact(values,['acrylicColor','acrylicOpacity'])||exact(values,['tintRed','tintGreen','tintBlue','tintAlpha']))&&
      Object.entries(values).every(([key,value])=>validGlassValue(key,value)));
  }
  if(action==='reset')return glassComponents.includes(fields?.component)&&(exact(fields,['component'])||
    (exact(fields,['component','target'])&&['glass','acrylic'].includes(fields.target)));
  return action==='set'&&exact(fields,['component','key','value','final'])&&glassComponents.includes(fields.component)&&
    validGlassValue(fields.key,fields.value)&&typeof fields.final==='boolean';
}
const validPaletteId=value=>Number.isInteger(value)&&value>0&&value<=2147483647;
export function validGlassSettingsState(message) {
  const keys=Object.keys(glassDefaults());
  const extra=Object.hasOwn(message??{},'paletteId')?['paletteId','paletteSaved']:[];
  return exact(message,['version','type','components','saved',...extra])&&message.version===1&&message.type==='glass-settings-state'&&
    (!extra.length||validPaletteId(message.paletteId)&&typeof message.paletteSaved==='boolean'&&(!message.paletteSaved||message.saved))&&
    typeof message.saved==='boolean'&&exact(message.components,glassComponents)&&
    glassComponents.every(component=>exact(message.components[component],keys)&&
      keys.every(key=>validGlassValue(key,message.components[component][key])));
}
