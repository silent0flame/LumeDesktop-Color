import {escapeHTML as h} from "./dom.js";
import {t} from "./localization.js";
import {wallpaperBytes,wallpaperCollection,wallpaperNotice,wallpaperPageSize} from "./wallpapers.js";
import {readTags,saveTags,editTags,tagIndex,randomPreview} from "./wallpaper-tags.js";

let initialTags;
const tagsFor=state=>state.folderBrowse.tags??(initialTags??=readTags());

const kindName=kind=>({image:t("图片","Image"),video:t("视频","Video"),scene:t("场景","Scene"),web:t("网页","Web")})[kind];
const playable=item=>["image","video"].includes(item.kind);
const selected=state=>state.wallpaper.displays.find(d=>d.id===state.wallpaperDisplay) || state.wallpaper.displays[0];
const tabs=()=>[["managed",t("已导入与下载","Imports")],["disk",t("本地文件夹","Folders")],
  ["engine","Wallpaper Engine"],["favorites",t("收藏","Favorites")],["recent",t("最近使用","Recent")]];
const option=(value,text,active)=>`<option value="${h(String(value))}"${active===value?" selected":""}>${h(text)}</option>`;
const button=(action,label,value="",extra="")=>`<button type="button" data-folder="${action}" data-key="${h(value)}" ${extra}>${h(label)}</button>`;
const star=(id,active)=>button("favorite",active?"♥":"♡",id,`class="folder-star" aria-label="${active?t("取消收藏","Unfavorite"):t("收藏","Favorite")}" aria-pressed="${active}"`);

export function localCollection(state) {
  const browse=state.folderBrowse;
  if(state.view!=="wallpaperLocal" || !browse || browse.source==="managed")return wallpaperCollection(state);
  const {folderItems=[],folders}=state.wallpaper;
  const filter=state.wallpaperBrowse.local;
  const favorites=new Set(folders?.favorites),recent=new Map(folders?.recent.map((id,i)=>[id,i]));
  const tags=tagsFor(state),index=tagIndex(tags);
  const tag=tags.some(row=>row.name===browse.tag)?browse.tag:"";
  const terms=filter.query.trim().normalize("NFC").toLowerCase().split(/\s+/).filter(Boolean);
  const root=folders?.roots.some(r=>r.id===browse.root)?browse.root:"";
  const items=folderItems.filter(item=>{
    if(root && item.rootId!==root)return false;
    if(browse.source==="favorites" && !favorites.has(item.id))return false;
    if(browse.source==="recent" && !recent.has(item.id))return false;
    if(browse.source==="engine" && !item.engine)return false;
    if(browse.source==="disk" && item.engine)return false;
    if(filter.kind!=="all"&&filter.kind!==item.kind)return false;
    const labels=index.get(item.id)||[];
    if(tag&&!labels.includes(tag))return false;
    if(!terms.length)return true;
    const text=[item.title,...labels].join(" ").normalize("NFC").toLowerCase();
    return terms.every(term=>text.includes(term));
  });
  const collator=new Intl.Collator(undefined,{numeric:true,sensitivity:"base"});
  items.sort((a,b)=>browse.source==="recent"?recent.get(a.id)-recent.get(b.id):
    (browse.sort==="newest"?b.modified-a.modified:browse.sort==="size"?b.bytes-a.bytes:0)||collator.compare(a.title,b.title));
  const pages=Math.max(1,Math.ceil(items.length/wallpaperPageSize)),page=Math.min(pages,filter.page);
  return {...filter,source:"folders",items:items.slice((page-1)*wallpaperPageSize,page*wallpaperPageSize),
    total:items.length,pages,page,favorites,root,tags,tag,index,matches:items};
}

export function folderTools(state,collection) {
  const {source,sort}=state.folderBrowse,info=state.wallpaper.folders;
  const disabled=info?.scanning?"disabled":"";
  const sortMenu=source==="recent"?"":`<select data-folder-select="sort" aria-label="${t("排序","Sort")}">
    ${option("newest",t("最新修改","Newest"),sort)}${option("title",t("名称","Name"),sort)}${option("size",t("文件大小","Size"),sort)}</select>`;
  const roots=(info?.roots||[]).filter(r=>!r.count || state.wallpaper.folderItems?.some(item=>
    item.rootId===r.id && (source==="engine"?item.engine:source==="disk"?!item.engine:true)));
  const filter=roots.length<2&&!collection.root?"":`<select data-folder-select="root" aria-label="${t("来源文件夹","Source folder")}">
    ${option("",t("所有目录","All folders"),collection.root)}${roots.map(r=>option(r.id,r.name,collection.root)).join("")}</select>`;
  const tagMenu=!collection.tags?.length?"":`<select data-folder-select="tag" aria-label="${t("按标签筛选","Filter by tag")}">
    ${option("",t("全部标签","All tags"),collection.tag)}${collection.tags.map(({name})=>option(name,name,collection.tag)).join("")}</select>`;
  const controls=source==="managed"?"":`<small>${collection.total} ${t("项","items")}</small>${filter}${sortMenu}${tagMenu}
    ${button("tags",t("管理标签","Manage tags"))}
    ${button("random",t("随机预览","Random preview"),"",collection.total?disabled:"disabled")}
    ${button("scanFolders",info?.scanning?t("扫描中…","Scanning…"):t("刷新","Refresh"),"",disabled)}`;
  return `<div class="folder-tabs">${tabs().map(([key,name])=>button("source",name,key,`aria-pressed="${key===source}"`)).join("")}</div>
    <div class="folder-tools">${controls}${button("manage",t("管理文件夹","Manage folders"))}
    ${button("addFolder",t("＋ 添加文件夹","＋ Add folder"),"",`class="folder-primary" ${disabled}`)}</div>`;
}

export function folderGrid(state,collection) {
  const info=state.wallpaper.folders;
  if(!collection.total) {
    const empty=collection.query||collection.kind!=="all"||collection.root||collection.tag?t("没有匹配的壁纸","No matching wallpapers"):
      ({disk:t("添加图片或视频所在的文件夹，原文件保留在原处。","Add a folder of images or videos. Files stay in place."),
        engine:t("未找到项目。可添加创意工坊的 431960 目录或包含 project.json 的文件夹。","Add a Workshop 431960 folder or a folder containing project.json."),
        favorites:t("点击文件夹壁纸上的爱心即可收藏。","Use the heart on a folder wallpaper to save it here."),
        recent:t("使用过的文件夹壁纸将在这里显示。","Wallpapers used from folders will appear here.")})[state.folderBrowse.source];
    return `<div class="empty folder-empty" role="status">${info?.scanning?t("正在读取壁纸…","Reading wallpapers…"):h(empty)}</div>`;
  }
  return collection.items.map(item=>{
    const active=state.wallpaper.displays.some(d=>d.wallpaperId===item.id&&["playing","paused"].includes(d.state));
    const poster=item.thumbnail?`<img src="${h(item.thumbnail)}" loading="lazy" decoding="async" alt="">`:"";
    const hover=item.kind==="video"&&item.url?` data-hover-video="${h(item.url)}"`:"";
    const labels=collection.index.get(item.id)||[];
    const badge=labels.length?`<span class="folder-tag" title="${h(labels.join(" · "))}">${h(labels[0])}${labels.length>1?` +${labels.length-1}`:""}</span>`:"";
    return `<article class="folder-tile">
      <button data-folder="detail" data-key="${item.id}" class="folder-cover"${hover} title="${h(item.title)}">
        <span class="folder-placeholder">${item.kind==="video"?"▷":kindName(item.kind)}</span>${poster}
        <span class="folder-caption"><strong>${h(item.title)}</strong><small>${kindName(item.kind)} · ${wallpaperBytes(item.bytes)}${badge}</small></span>
        ${active?`<span class="folder-active">${t("使用中","In use")}</span>`:""}
      </button>${star(item.id,collection.favorites.has(item.id))}</article>`;
  }).join("");
}

function manageFolders(state) {
  const info=state.wallpaper.folders;
  const disabled=info?.scanning?"disabled":"";
  const active=state.wallpaper.displays.filter(d=>d.wallpaperId.startsWith("mount-")).map(d=>{
    const current=state.wallpaper.folderItems?.find(item=>item.id===d.wallpaperId);
    return `<li><span>${h(d.name)}<small>${h(current?.title||t("文件无法访问","File unavailable"))}</small></span>
      ${button("stop",t("停止播放和轮换","Stop playback and shuffle"),d.id)}</li>`;
  }).join("");
  const roots=(info?.roots||[]).map(r=>`<li><span>${h(r.name)}<small>${r.online?`${r.count} ${t("项","items")}`:t("无法访问","Offline")}</small></span>
    ${r.automatic?`<small>${t("自动发现","Discovered")}</small>`:button("removeFolder",t("取消关联","Disconnect"),r.id,disabled)}</li>`).join("");
  return `<h2>${t("管理壁纸文件夹","Wallpaper folders")}</h2>
    <p>${t("只读扫描子文件夹。取消关联会保留全部原文件。","Folders are read recursively. Disconnecting keeps all original files.")}</p>
    <label><input type="checkbox" data-folder-select="discover" ${info?.discover!==false?"checked":""} ${disabled}>
    ${t("自动查找 Steam 创意工坊和程序附近的壁纸目录","Discover Steam Workshop and nearby wallpaper folders")}</label>
    <ul>${active}${roots}</ul>
    <p role="status">${info?.truncated?t("已达到扫描上限，请缩小目录范围。","Scan limit reached. Select smaller folders."):""}
    ${info?.skipped?t(`已跳过 ${info.skipped} 个不完整、不可读或不支持的项目。`,`Skipped ${info.skipped} incomplete, inaccessible or unsupported items.`):""}</p>
    <div class="folder-row">${button("addFolder",t("＋ 添加文件夹","＋ Add folder"),"",`class="folder-primary" ${disabled}`)}
    ${button("scanFolders",info?.scanning?t("扫描中…","Scanning…"):t("重新扫描","Rescan"),"",disabled)}</div>`;
}
const tagInput=(name="")=>`<input data-tag-input maxlength="32" autocomplete="off" value="${h(name)}"
  aria-label="${name?h(t(`重命名标签 ${name}`,`Rename tag ${name}`)):t("标签名称","Tag name")}"
  placeholder="${t("输入标签名称","Enter a tag name")}">`;
const addTag=id=>`<div class="folder-row folder-tag-editor">${tagInput()}
  ${button("newTag",id?t("创建并添加","Create and add"):t("创建标签","Create tag"),id)}</div>`;
function manageTags(state) {
  const rows=tagsFor(state).map(({name,ids})=>`<li class="folder-tag-editor">
    ${state.folderBrowse.confirmTag===name?
      `<strong>${h(t(`删除标签“${name}”？`,`Delete tag “${name}”?`))}</strong>
      ${button("confirmTag",t("取消","Cancel"))}${button("deleteTag",t("确认删除","Delete tag"),name)}`:
      `${tagInput(name)}<small>${ids.length} ${t("项","items")}</small>
      ${button("renameTag",t("重命名","Rename"),name)}${button("confirmTag",t("删除","Delete"),name)}`}
  </li>`).join("");
  return `<h2>${t("管理壁纸标签","Manage wallpaper tags")}</h2>
    <p>${t("打开壁纸详情即可添加多个标签。搜索框支持壁纸名称和标签。标签仅保存在本机，删除标签会保留原文件。",
      "Add tags in wallpaper details and search by title or tag. Tags are saved locally. Deleting a tag keeps the files.")}</p>
    ${addTag("")}${rows?`<ul>${rows}</ul>`:""}`;
}
function detailTags(state,id) {
  const chips=tagsFor(state).map(({name,ids})=>button("toggleTag",name,name,
    `aria-pressed="${ids.includes(id)}"`)).join("");
  return `<section class="folder-tags"><strong>${t("标签","Tags")}</strong>
    ${chips?`<div class="folder-row">${chips}</div>`:""}${addTag(id)}</section>`;
}
function engineMonitor(state,display) {
  if(!display)return null;
  if(display.engineMonitor!==undefined)return display.engineMonitor;
  if(state.wallpaper.displays.length===1)return 0;
  const pairing=state.folderBrowse.monitor;
  return pairing?.display===display.id?pairing.index:null;
}
function detailControls(state,item) {
  const {folders,displays,playerAvailable}=state.wallpaper;
  const display=selected(state),mine=display?.wallpaperId===item.id;
  const monitor=engineMonitor(state,display);
  const manual=displays.length>1&&display?.engineMonitor===undefined;
  const minutes=folders.rotations.find(row=>row.display===display?.id)?.minutes||0;
  const displayPicker=`<select data-folder-select="display" aria-label="${t("显示器","Display")}">
    ${displays.map((screen,i)=>option(screen.id,`${screen.primary?t("主屏","Primary"):i+1} · ${screen.name} · ${screen.width}×${screen.height}`,display?.id)).join("")}</select>`;
  const player=playable(item)?`<div class="folder-row">${displayPicker}
    ${button("apply",mine?t("重新应用","Reapply"):t("应用壁纸","Apply wallpaper"),item.id,
    `class="folder-primary" ${!display||(!playerAvailable&&item.kind==="video")?"disabled":""}`)}
    ${displays.length>1?button("applyAll",t("应用到全部","Apply to all"),item.id):""}
    ${mine&&display.state!=="failed"?button(display.state==="paused"?"resume":"pause",display.state==="paused"?t("继续","Resume"):t("暂停","Pause"),display.id):""}
    ${mine?button("stop",t("停止","Stop"),display.id):""}</div>
    ${mine?`<label>${t("随机轮换收藏的图片和视频","Shuffle favorite pictures and videos")}
      <select data-folder-select="rotation">${[0,5,15,30,60].map(n=>option(n,n?t(`每 ${n} 分钟`,`Every ${n} min`):t("关闭","Off"),minutes)).join("")}</select></label>`:""}`:"";
  const pairing=manual?`<select data-folder-select="monitor" aria-label="Wallpaper Engine">
    ${option("",t("选择对应的 WE 屏幕","Match a WE screen"),monitor??"")}
    ${displays.slice(0,32).map((_,i)=>option(i,t(`WE 屏幕 ${i+1}`,`WE screen ${i+1}`),monitor)).join("")}</select>`:"";
  const engine=item.engine?`<div class="folder-row">
    ${playable(item)?"":displayPicker}${pairing}
    ${button("openEngine",display?.openingEngine?t("正在切换…","Switching…"):t("用 Wallpaper Engine 打开","Open in Wallpaper Engine"),
      item.id,monitor===null||display?.openingEngine?"disabled":"")}
    ${!mine&&display?.wallpaperId&&!display.openingEngine?button("stop",
      t("停止此屏幕的 verse 壁纸","Stop verse on this display"),display.id,"data-folder-release"):""}
    </div><p>${!folders.engineRunning?t("如未启动 Wallpaper Engine，请先启动再刷新。","Start Wallpaper Engine and refresh if needed."):
      manual?t("请选择与上方显示器对应的 WE 屏幕。","Match the selected display to its WE screen."):
      t("已匹配所选显示器。","The selected display is matched.")}
    ${display?.wallpaperId?t("打开命令成功发送后，仅停止此屏幕的 verse 壁纸和轮换。","Once the command succeeds, only this display’s verse wallpaper and shuffle will stop."):""}</p>`:"";
  return `<div class="folder-title"><h2>${h(item.title)}</h2>${star(item.id,folders.favorites.includes(item.id))}</div>
    <small>${kindName(item.kind)} · ${wallpaperBytes(item.bytes)} · ${h(folders.roots.find(r=>r.id===item.rootId)?.name||"")}</small>
    ${player}${engine}
    <div class="folder-row">${button("revealFile",t("在资源管理器中显示","Show in File Explorer"),item.id,folders.scanning?"disabled":"")}
    ${item.url||item.thumbnail?button("color",t("从壁纸取色并预览桌面外观","Preview desktop style from wallpaper")):""}
    ${state.folderBrowse.random?button("random",t("再选一张","Pick another"),"",folders.scanning?"disabled":""):""}</div>
    ${detailTags(state,item.id)}`;
}

export function syncFolderDialog(list,state) {
  const dialog=list?.querySelector("[data-folder-dialog]");
  if(!dialog)return;
  const {manage,detail}=state.folderBrowse;
  const item=detail&&state.wallpaper.folderItems?.find(row=>row.id===detail);
  if(!manage&&!item) {
    dialog.querySelector("video")?.pause();
    if(dialog.open)dialog.close();
    dialog.replaceChildren();delete dialog.dataset.current;
    return;
  }
  const key=manage?"manage":item.id+item.url+item.thumbnail;
  if(dialog.dataset.current!==key) {
    dialog.dataset.current=key;
    const video=item?.kind==="video" && item.url;
    const image=item?.thumbnail?`<img crossorigin="anonymous" src="${h(item.thumbnail)}" alt="">`:"";
    const preview=video?`<video crossorigin="anonymous" controls muted autoplay loop playsinline src="${h(item.url)}" poster="${h(item.thumbnail)}"></video>`:image;
    dialog.innerHTML=button("close","×","",`class="folder-close" aria-label="${t("关闭","Close")}"`)+
      (manage?"":`<div class="folder-preview">${preview||kindName(item.kind)}<small hidden>${t("此格式无法预览，可尝试直接应用。","Preview unavailable. Try applying directly.")}</small></div>`)+
      '<div class="folder-controls"></div><p class="folder-feedback" role="status"></p>';
  }
  const controls=dialog.querySelector(".folder-controls");
  const markup=manage==="tags"?manageTags(state):manage?manageFolders(state):detailControls(state,item);
  if(controls.dataset.markup!==markup){
    // Keep the edited row visible when rebuilding a long tag list.
    const selector=manage==="tags"?"ul":".folder-tags .folder-row:not(.folder-tag-editor)";
    const scroll=controls.querySelector(selector)?.scrollTop;
    controls.innerHTML=markup;controls.dataset.markup=markup;
    const rows=controls.querySelector(selector);
    if(rows&&scroll)rows.scrollTop=scroll;
  }
  dialog.querySelector(".folder-feedback").textContent=[wallpaperNotice(state),state.folderBrowse.feedback].filter(Boolean).join(" ");
  if(!dialog.open)dialog.showModal();
}

function sampleColor(media) {
  if(!media||media.hidden||!(media.naturalWidth||media.videoWidth))return "";
  const canvas=document.createElement("canvas");
  canvas.width=canvas.height=32;
  const context=canvas.getContext("2d");
  context.drawImage(media,0,0,32,32);
  const pixels=context.getImageData(0,0,32,32).data;
  const bins=new Map();
  for(let i=0;i<pixels.length;i+=4){
    if(pixels[i+3]<128)continue;
    const r=pixels[i],g=pixels[i+1],b=pixels[i+2];
    const chroma=Math.max(r,g,b)-Math.min(r,g,b);
    const key=(r>>5)*64+(g>>5)*8+(b>>5);
    const bin=bins.get(key)||{sum:[0,0,0],count:0,score:0};
    bin.count++;bin.score+=1+chroma/20;
    bin.sum[0]+=r;bin.sum[1]+=g;bin.sum[2]+=b;bins.set(key,bin);
  }
  const best=[...bins.values()].sort((a,b)=>b.score-a.score)[0];
  return best?"#"+best.sum.map(value=>Math.round(value/best.count).toString(16).padStart(2,"0")).join(""):"";
}

export function mountFolderBrowser(root,getState,dispatch,send,previewColor) {
  const browse=(patch,first=false)=>dispatch({type:"folder-browse",patch:{feedback:"",...patch},first});
  const close=()=>browse({manage:false,detail:"",random:false,confirmTag:""});
  let hoverTimer,hoverCard;
  function stopHover() {
    clearTimeout(hoverTimer);
    const video=hoverCard?.querySelector("video");
    if(video){video.pause();video.removeAttribute("src");video.load();video.remove();}
    hoverCard=null;
  }
  root.addEventListener("pointerover",event=>{
    const card=event.target.closest("[data-hover-video]");
    if(!card || card===hoverCard || event.pointerType==="touch")return;
    stopHover();hoverCard=card;
    hoverTimer=setTimeout(()=>{
      if(!card.isConnected||document.hidden||!getState().visible)return;
      const video=document.createElement("video");
      video.muted=true;video.loop=true;video.playsInline=true;video.src=card.dataset.hoverVideo;
      card.querySelector(".folder-caption").before(video);
      video.play().catch(()=>video.remove());
    },350);
  });
  root.addEventListener("pointerout",event=>{
    if(hoverCard&&!hoverCard.contains(event.relatedTarget))stopHover();
  });
  root.addEventListener("cancel",event=>{
    if(event.target.matches("[data-folder-dialog]")){event.preventDefault();close();}
  },true);
  root.addEventListener("keydown",event=>{
    if(event.key!=="Enter"||event.isComposing||!event.target.matches("[data-tag-input]"))return;
    event.preventDefault();
    event.target.closest(".folder-tag-editor").querySelector("[data-folder]").click();
  });
  root.addEventListener("error",event=>{
    if(suspended.has(event.target))return;
    const preview=event.target.closest?.(".folder-preview");
    if(preview){event.target.hidden=true;preview.querySelector("small").hidden=false;}
    if(event.target.matches?.(".folder-cover img"))event.target.hidden=true;
  },true);
  root.addEventListener("click",event=>{
    const button=event.target.closest("[data-folder]");
    if(!button||button.disabled)return;
    stopHover();
    const {folder:action,key}=button.dataset,state=getState(),info=state.wallpaper.folders;
    const display=selected(state)?.id;
    if(action==="source"||action==="manage") {
      const manage=action==="manage";
      browse(manage?{manage:true,detail:""}:{source:key,root:"",tag:"",manage:false,detail:""},true);
      if((manage||key!=="managed")&&!info?.loaded&&!info?.scanning)send("scanFolders");
    } else if(action==="close")close();
    else if(action==="detail")browse({detail:key,manage:false,random:false,monitor:null});
    else if(action==="random") {
      const matches=localCollection(state).matches||[];
      const detail=randomPreview(matches,state.folderBrowse.lastRandom);
      // Like opening a tile, preview never sends playback or WE commands.
      if(detail)browse({detail,manage:false,random:matches.length>1,lastRandom:detail,monitor:null});
      else browse({random:false,feedback:t("没有匹配的壁纸","No matching wallpapers")});
    }
    else if(action==="tags")browse({manage:"tags",detail:"",confirmTag:""});
    else if(action==="confirmTag")browse({confirmTag:key});
    else if(["newTag","renameTag","toggleTag","deleteTag"].includes(action)) {
      const view=state.folderBrowse;
      if(action==="deleteTag"&&key!==view.confirmTag)return;
      const input=button.closest(".folder-tag-editor")?.querySelector("[data-tag-input]");
      const tags=editTags(tagsFor(state),action,action==="newTag"?input.value:key,
        action==="renameTag"?input.value:view.detail);
      if(!tags) {
        browse({feedback:action==="toggleTag"?t("标签关联已达上限，请先移除部分关联。",
          "Tag assignment limit reached. Remove some assignments first."):
          t("请使用不重复的标签名，限 1–32 个字符，不能包含路径分隔符或控制字符。最多 64 个标签。",
          "Use a unique name with 1–32 characters, without path separators or control characters. Limit 64 tags.")});
        return;
      }
      const patch={tags,confirmTag:""};
      if(view.tag===key&&action==="renameTag")patch.tag=input.value.trim().normalize("NFC");
      if(view.tag===key&&action==="deleteTag")patch.tag="";
      if(!saveTags(tags))patch.feedback=t("本机存储不可用，标签更改仅在本次会话生效。",
        "Local storage unavailable. Tag changes will only last for this session.");
      browse(patch);
    }
    else if(action==="color") {
      let color="";
      try{color=sampleColor(root.querySelector(".folder-preview :is(img,video)"));}catch{}
      if(!color||!previewColor(color))browse({feedback:t("预览还未就绪，请稍后重试。","Preview unavailable. Try again shortly.")});
    }
    else if(action==="addFolder") {
      if(!state.folderBrowse.manage)browse({manage:true,detail:""});
      send(action);
    }else if(action==="scanFolders")send(action);
    else if(action==="removeFolder") {browse({root:""});send(action,{id:key});}
    else if(action==="revealFile"){browse({feedback:""});send(action,{id:key});}
    else if(action==="favorite")send("folderFavorite",{id:key,value:!info.favorites.includes(key)});
    else if(action==="openEngine") {
      const value=engineMonitor(state,selected(state));
      if(display&&value!==null&&send(action,{id:key,display,value})){
        root.querySelector(".folder-preview video")?.pause();
        browse({feedback:t("已向 Wallpaper Engine 发送打开请求。","Sent the request to Wallpaper Engine.")});
      }
    }else if(action==="apply")send(action,{id:key,display});
    else if(action==="applyAll")send(action,{id:key});
    else if(["pause","resume","stop"].includes(action))send(action,{display:key});
  });
  root.addEventListener("change",event=>{
    const {value,checked,dataset}=event.target;
    switch(dataset.folderSelect) {
      case "sort":case "root":case "tag":browse({[dataset.folderSelect]:value},true);break;
      case "display":dispatch({type:"wallpaper-display",display:value});break;
      case "monitor":browse({monitor:value===""?null:{display:selected(getState()).id,index:Number(value)}});break;
      case "rotation":send("folderRotation",{display:selected(getState()).id,value:Number(value)});break;
      case "discover":send("discoverFolders",{value:checked});break;
    }
  });
  // A hidden gallery can be rebuilt by a scan. Never retain detached tiles.
  const suspended=new WeakMap();
  let hasSuspendedMedia=false;
  return {setVisible(visible){
    if(visible&&!hasSuspendedMedia)return;
    if(!visible){
      stopHover();
      if(getState().view!=="wallpaperLocal")return;
    }
    for(const media of root.querySelectorAll(".folder-cover img, .folder-preview img, .folder-preview video")){
      const saved=suspended.get(media);
      if(visible){
        if(!saved)continue;
        suspended.delete(media);
        if(saved.poster)media.poster=saved.poster;
        media.src=saved.src;
        if(saved.time)media.currentTime=saved.time;
      }else if(!saved&&media.hasAttribute("src")){
        hasSuspendedMedia=true;
        suspended.set(media,{src:media.getAttribute("src"),poster:media.getAttribute("poster"),time:media.currentTime});
        media.removeAttribute("src");
        if(media.tagName==="VIDEO"){
          media.pause();
          media.autoplay=false;
          media.removeAttribute("poster");
          media.load();
        }
      }
    }
    if(visible)hasSuspendedMedia=false;
  }};
}
